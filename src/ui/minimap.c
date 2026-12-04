/* =============================================================================
 * ui/minimap.c: a map of a whole world in a HUD corner (see minimap.h)
 * ============================================================================= */

#include "ui/minimap.h"

#include "physics/wrap.h"
#include "render/neon.h"

Minimap minimap_place(float right, float top, float size, int corners, float world)
{
    /* A grid of no corners or a world of no width would divide by zero later: one corner, one unit. */
    return (Minimap){ .left = right - size, .right = right, .top = top, .size = size,
                      .corners = SDL_max(corners, 1), .world = world > 0.0f ? world : 1.0f };
}

void minimap_back(const Minimap *m, Renderer *r, Color back)
{
    renderer_rect(r, vec2(m->left + m->size * 0.5f, m->top + m->size * 0.5f), m->size, m->size, back);
}

void minimap_cells(const Minimap *m, Renderer *r, int cells, MinimapCell query, const void *ctx)
{
    if (cells <= 0) return;
    const float cell = m->size / (float)cells;
    for (int y = 0; y < cells; y++) {
        for (int x = 0; x < cells; x++) {
            Color c;
            if (!query(ctx, x, y, &c)) continue;
            /* Row y is drawn at the bottom minus y: the world's north is up. */
            renderer_rect(r, vec2(m->left + ((float)x + 0.5f) * cell, m->top + m->size - ((float)y + 0.5f) * cell), cell, cell, c);
        }
    }
}

Vec2 minimap_world(const Minimap *m, float x, float z)
{
    return vec2(m->left + wrap_share(x, m->world) * m->size, m->top + m->size - wrap_share(z, m->world) * m->size);
}

Vec2 minimap_corner(const Minimap *m, int i, int j)
{
    const float tile = m->size / (float)m->corners;
    return vec2(m->left + ((float)i) * tile, m->top + m->size - ((float)j) * tile);
}

void minimap_blips(const Minimap *m, Renderer *r, const HudBlip *blips, int count)
{
    for (int k = 0; k < count; k++) {
        renderer_rect(r, minimap_world(m, blips[k].pos.x, blips[k].pos.z), blips[k].size, blips[k].size, blips[k].color);
    }
}

void minimap_frame(const Minimap *m, Renderer *r, float width, Color color)
{
    const float right = m->right;
    const Vec2 frame[4] = { { m->left, m->top }, { right, m->top }, { right, m->top + m->size }, { m->left, m->top + m->size } };
    neon_poly(r, frame, 4, vec2(0.0f, 0.0f), width, color);
}
