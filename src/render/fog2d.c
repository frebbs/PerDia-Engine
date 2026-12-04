/* =============================================================================
 * render/fog2d.c: darkness over a flat world, with lights (see fog2d.h)
 *
 * The light is a pure function of a point and the lights. The overlay
 * samples it at the corners of a grid of cells laid over the view and draws
 * each cell as one renderer_rect_gradient (6 vertices), or as four smaller
 * ones where the light changes fast inside it (the edge of a hole). The
 * budget is checked BEFORE a cell is split: a split is allowed only while
 * the vertices used so far, the split's 24 and 6 for every cell still to
 * come fit in max_vertices, so the whole overlay always fits.
 * ============================================================================= */

#include "render/fog2d.h"

#include <SDL3/SDL.h>

/* A cell all of whose samples have at most this much darkness is not drawn. */
static const float CLEAR_ENOUGH = 0.002f;

/* A view with a corner this far from the origin (or farther, or not a
 * number) gets no overlay: a cell's corner there times a cell's size would
 * no longer fit a float. */
static const float VIEW_FAR = 1.0e30f;

Fog2d fog2d_default(void)
{
    Fog2d f;
    SDL_zero(f);   /* every byte 0 first, padding too, then the fields that are not 0 */
    f.floor = 0.0f;
    f.dark = (Color){ 0.0f, 0.0f, 0.0f, 1.0f };
    f.cell = 64.0f;
    f.split = 0.2f;
    f.max_vertices = 12000;
    return f;
}

float fog2d_light_one(const Fog2dLight *light, Vec2 p)
{
    const float span = SDL_max(light->sight - light->clear, 1.0f);   /* never divide by 0 */
    const Vec2 d = vec2_sub(p, light->pos);
    const float reach = light->clear + span;
    const float d2 = d.x * d.x + d.y * d.y;
    if (d2 >= reach * reach) return 0.0f;   /* beyond its sight: no square root needed */
    const float t = clampf((SDL_sqrtf(d2) - light->clear) / span, 0.0f, 1.0f);
    return clampf(light->strength, 0.0f, 1.0f) * (1.0f - smoothstepf(t));
}

float fog2d_light(const Fog2d *fog, const Fog2dLight *lights, int count, Vec2 p)
{
    float k = clampf(fog->floor, 0.0f, 1.0f);
    for (int i = 0; i < count && lights != NULL; i++) {
        k = SDL_max(k, fog2d_light_one(&lights[i], p));   /* the brightest light wins */
    }
    return k;
}

Color fog2d_fade(Color c, float k)
{
    c.r *= k;
    c.g *= k;
    c.b *= k;
    c.a *= k;
    return c;
}

/* The darkness at a light of 'k': the fog's colour with an opacity of
 * 1 - k. The batch's shader multiplies the colour by that opacity itself
 * (premultiplied blending: what is under keeps 1 - opacity of its own). */
static Color dark_at(const Fog2d *fog, float k)
{
    return (Color){ fog->dark.r, fog->dark.g, fog->dark.b, 1.0f - k };
}

/* Everything one overlay needs while it walks the grid; a local of
 * fog2d_draw_darkness, passed by pointer so the helpers stay short. */
typedef struct Fog2dPass {
    Renderer         *r;
    const Fog2d      *fog;
    const Fog2dLight *lights;
    int               count;
    Uint32            used;    /* vertices added so far */
    int               quads;   /* quads drawn so far */
} Fog2dPass;

/* One quad from 'tl' to 'br' with the lights 'k' at its corners (top-left,
 * top-right, bottom-right, bottom-left: renderer_rect_gradient's order).
 * Nothing is drawn when every corner is clear. */
static void draw_quad(Fog2dPass *p, Vec2 tl, Vec2 br, const float k[4])
{
    const float least = SDL_min(SDL_min(k[0], k[1]), SDL_min(k[2], k[3]));
    if (1.0f - least <= CLEAR_ENOUGH) return;
    const Color corners[4] = { dark_at(p->fog, k[0]), dark_at(p->fog, k[1]), dark_at(p->fog, k[2]), dark_at(p->fog, k[3]) };
    renderer_rect_gradient(p->r, tl, br, corners);
    p->used += 6;
    p->quads++;
}

/* One cell of the grid. 'left' is the number of cells still to come after
 * this one: the budget keeps 6 vertices for each. */
static void draw_cell(Fog2dPass *p, Vec2 tl, float size, Uint32 left)
{
    const float h = size * 0.5f;
    /* The light at nine points, row by row: corners, edge middles, the middle. */
    float k[9];
    for (int i = 0; i < 9; i++) {
        const int col = i % 3, row = i / 3;   /* whole numbers first: the column and row of the sample */
        const Vec2 at = vec2(tl.x + h * (float)col, tl.y + h * (float)row);
        k[i] = fog2d_light(p->fog, p->lights, p->count, at);
    }
    float most = k[0], least = k[0];
    for (int i = 1; i < 9; i++) {
        most = SDL_max(most, k[i]);
        least = SDL_min(least, k[i]);
    }
    if (1.0f - least <= CLEAR_ENOUGH) return;   /* all lit: nothing to darken */

    const bool fits = (Uint64)p->used + 24u + 6u * (Uint64)left <= (Uint64)p->fog->max_vertices;
    if (most - least > p->fog->split && fits) {
        /* Four quarters; quarter (qx, qy) has its top-left sample at index qy*3 + qx. */
        for (int q = 0; q < 4; q++) {
            const int qx = q % 2, qy = q / 2, i = qy * 3 + qx;
            const float c[4] = { k[i], k[i + 1], k[i + 4], k[i + 3] };
            const Vec2 qtl = vec2(tl.x + h * (float)qx, tl.y + h * (float)qy);
            draw_quad(p, qtl, vec2(qtl.x + h, qtl.y + h), c);
        }
        return;
    }
    const float c[4] = { k[0], k[2], k[8], k[6] };
    draw_quad(p, tl, vec2(tl.x + size, tl.y + size), c);
}

/* The grid for the view: whole-number cell counters from a grid line at or
 * before the view's corner (one cell wider each way, the camera moves
 * between ticks), so the cells stay put in the world. Too many cells for
 * the budget: twice as big, until they fit (a far zoomed-out view).
 *
 * The counting is done in 'double' BEFORE anything becomes an int: a view
 * a long way from the origin would otherwise be cast to an int it does not
 * fit in, which C leaves undefined. Once a cell is as wide as the view, the
 * view lies across at most two cells each way: four with the one added on
 * each side, 16 cells in all, FOG2D_MIN_VERTICES vertices. So a budget of
 * at least that many finds its grid, and the search ends: a view within
 * VIEW_FAR needs about a hundred doublings at most. FOG2D_MAX_DOUBLINGS
 * says so in the loop itself, so that no input can make it run on (2 to
 * that power is past the largest float). 'edges' (the caller's four ints)
 * gets the first and the one-past-last column, then the same for the
 * rows. False: no grid. */
static bool grid_for_view(const Fog2d *fog, Vec2 view_min, Vec2 view_max, float *cell_out, int edges[4])
{
    const double most = 1.0e9;   /* a cell counter this big still fits an int */
    /* '!(a < b)' is also true for a NaN, which fails every comparison. */
    if (!(SDL_fabsf(view_min.x) < VIEW_FAR && SDL_fabsf(view_min.y) < VIEW_FAR &&
          SDL_fabsf(view_max.x) < VIEW_FAR && SDL_fabsf(view_max.y) < VIEW_FAR)) return false;
    float cell = SDL_max(fog->cell, 1.0f);
    for (int tries = 0; tries < FOG2D_MAX_DOUBLINGS; tries++, cell *= 2.0f) {
        const double c0 = (double)SDL_floorf(view_min.x / cell) - 1.0, c1 = (double)SDL_ceilf(view_max.x / cell) + 1.0;
        const double r0 = (double)SDL_floorf(view_min.y / cell) - 1.0, r1 = (double)SDL_ceilf(view_max.y / cell) + 1.0;
        if (!(SDL_fabs(c0) < most && SDL_fabs(c1) < most && SDL_fabs(r0) < most && SDL_fabs(r1) < most)) continue;
        const double cells = SDL_max(c1 - c0, 0.0) * SDL_max(r1 - r0, 0.0);
        if (cells * 6.0 > (double)fog->max_vertices) continue;
        *cell_out = cell;
        edges[0] = (int)c0;
        edges[1] = (int)c1;
        edges[2] = (int)r0;
        edges[3] = (int)r1;
        return true;
    }
    return false;
}

int fog2d_draw_darkness(Renderer *r, const Fog2d *fog, const Fog2dLight *lights, int count,
                        Vec2 view_min, Vec2 view_max)
{
    if (r == NULL || fog == NULL || fog->max_vertices < FOG2D_MIN_VERTICES) return 0;
    float cell = 0.0f;
    int edges[4] = { 0, 0, 0, 0 };
    if (!grid_for_view(fog, view_min, view_max, &cell, edges)) return 0;
    const int c0 = edges[0], c1 = edges[1], r0 = edges[2], r1 = edges[3];
    if (c1 <= c0 || r1 <= r0) return 0;   /* a view given inside out: no cells */

    Fog2dPass p = { r, fog, lights, count, 0, 0 };
    const Uint32 total = (Uint32)(c1 - c0) * (Uint32)(r1 - r0);
    Uint32 index = 0;
    for (int row = r0; row < r1; row++) {
        for (int col = c0; col < c1; col++) {
            index++;
            draw_cell(&p, vec2((float)col * cell, (float)row * cell), cell, total - index);
        }
    }
    return p.quads;
}
