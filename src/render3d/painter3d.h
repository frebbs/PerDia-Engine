/* =============================================================================
 * render3d/painter3d.h: drawing far things first
 *
 * The renderer has no depth buffer: whatever is drawn last covers what was
 * drawn before. So a 3D scene is drawn FAR TO NEAR (the "painter's
 * algorithm", as an artist paints the background first). The Painter3 is a
 * list of things to draw, each with its depth (render3d/view3d.h,
 * view3_depth); painter3_sort puts the farthest first, and the caller then
 * draws them in that order.
 *
 * An item only says WHAT to draw by two numbers the caller chooses: a
 * 'kind' (a land tile, a tree, the craft...) and an 'index' (which one).
 * The Painter3 never draws anything itself, so it knows nothing of any
 * game.
 *
 * The depth is any number where larger means farther; the usual one is the
 * depth of the thing's centre along the view. For spheres that are big on
 * the screen (a planet flown low over, a moon passing behind its edge) that
 * key is wrong: render3d/farscale3d.h gives distance keys that are right
 * for them, for a painter whose every item uses them.
 *
 * Ownership: the caller owns the Painter3 and its fixed array (no malloc).
 * It is big (PAINTER3_MAX items), so keep it in static memory.
 *
 * Used by orbit/ and tests/test_land3d.c (the land, landdraw.h, and
 * particles, particle3d.h, go into the same list). A fixed array with a
 * count, owned by the caller, emptied every frame; nothing is allocated.
 *
 * Example (from orbit/game/scene_draw.c; 'painter' is a static Painter3):
 *     painter3_clear(&painter);
 *     if (s->active) painter3_add(&painter, view3r_depth(v, s->pos), DRAW_SHOT, (Uint32)i);
 *     particles3_add_to_painter(&w->fx, &painter, &v->base, DRAW_FX, 0.0f, alpha);
 *     painter3_sort(&painter);
 *     for (int k = 0; k < painter.count; k++) draw_item(w, r, &view, &painter.items[k], alpha);
 * ============================================================================= */
#pragma once

#include <stdbool.h>
#include <SDL3/SDL_stdinc.h>

/* The most items in one frame's list. An item is 16 bytes, so a Painter3
 * is about 128 KB: too big for the stack, hence static memory. */
enum { PAINTER3_MAX = 8192 };

/* One thing to draw: its depth and the caller's two numbers naming it. */
typedef struct Painter3Item {
    float  depth;    /* how far along the view: larger is drawn earlier */
    Uint32 order;    /* the order it was added in: equal depths keep it */
    Uint16 kind;     /* the caller's: what sort of thing */
    Uint32 index;    /* the caller's: which one */
} Painter3Item;

/* The list: items[0 .. count-1] are this frame's (after painter3_sort,
 * farthest first). Read 'items' and 'count' directly to draw them. A
 * zeroed Painter3 (as a static variable starts) is an empty list. */
typedef struct Painter3 {
    Painter3Item items[PAINTER3_MAX];
    int count;
    int dropped;     /* items refused this frame: the list was full, or the depth was not a number (should stay 0) */
} Painter3;

/* Empties the list for a new frame: 'count' and 'dropped' back to 0. */
void painter3_clear(Painter3 *p);

/* Adds one thing. A BIAS is often wanted: something standing ON a tile
 * (a tree, a shadow) is given a depth a little smaller than the tile's, by
 * the caller, so it is drawn after it. False (and counted in 'dropped')
 * when the list is full, or when 'depth' is not a number (NaN, the result
 * of 0 / 0 and the like): a NaN is neither nearer nor farther than
 * anything, so it has no place in a sorted list. */
bool painter3_add(Painter3 *p, float depth, Uint16 kind, Uint32 index);

/* Sorts the list: the farthest first; equal depths in the order added. */
void painter3_sort(Painter3 *p);
