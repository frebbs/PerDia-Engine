/* =============================================================================
 * render/shape.c: a picture made of basic parts (see shape.h)
 * ============================================================================= */

#include "render/shape.h"

#include <SDL3/SDL.h>
#include "render/neon.h"

/* A circle is drawn as this many short lines. */
enum { RING_POINTS = 16 };

void shape_draw(Renderer *r, const Shape *shape, Vec2 pos, float scale, float brightness, float line_width)
{
    for (int i = 0; i < shape->count; i++) {
        const ShapePart *p = &shape->parts[i];   /* '&': a pointer to the part, so the struct is not copied each time round */
        const Color c = color_scale(p->color, brightness);
        /* The part's two points, out of the shape's units and into the game's. */
        const Vec2 a = vec2(pos.x + p->x0 * scale, pos.y + p->y0 * scale);
        const Vec2 b = vec2(pos.x + p->x1 * scale, pos.y + p->y1 * scale);
        switch (p->kind) {
        case SHAPE_LINE:
            neon_line(r, a, b, line_width, c);
            break;
        case SHAPE_BOX: {
            const Vec2 corners[4] = { { a.x, a.y }, { b.x, a.y }, { b.x, b.y }, { a.x, b.y } };
            neon_poly(r, corners, 4, vec2(0.0f, 0.0f), line_width, c);
            break;
        }
        case SHAPE_FILL:
            renderer_rect(r, vec2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), SDL_fabsf(b.x - a.x), SDL_fabsf(b.y - a.y), c);
            break;
        case SHAPE_RING: {
            Vec2 ring[RING_POINTS];
            const float radius = p->x1 * scale;
            for (int k = 0; k < RING_POINTS; k++) {
                const float angle = (float)k / (float)RING_POINTS * 2.0f * SDL_PI_F;
                ring[k] = vec2(SDL_cosf(angle) * radius, SDL_sinf(angle) * radius);
            }
            neon_poly(r, ring, RING_POINTS, a, line_width, c);
            break;
        }
        case SHAPE_TRIANGLE: {
            const Vec2 corners[3] = { { a.x, a.y }, { b.x, a.y }, { (a.x + b.x) * 0.5f, b.y } };
            neon_poly(r, corners, 3, vec2(0.0f, 0.0f), line_width, c);
            break;
        }
        }
    }
}
