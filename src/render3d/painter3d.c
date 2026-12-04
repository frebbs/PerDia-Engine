/* =============================================================================
 * render3d/painter3d.c: the far-to-near list (see painter3d.h)
 * ============================================================================= */

#include "render3d/painter3d.h"

#include <SDL3/SDL.h>
#include "core/sort.h"   /* sort_array: sorts without allocating */

void painter3_clear(Painter3 *p)
{
    p->count = 0;
    p->dropped = 0;
}

bool painter3_add(Painter3 *p, float depth, Uint16 kind, Uint32 index)
{
    /* 'depth != depth' is true only for NaN: the one value not equal to itself. */
    if (p->count >= PAINTER3_MAX || depth != depth) {
        p->dropped++;
        return false;
    }
    p->items[p->count] = (Painter3Item){ .depth = depth, .order = (Uint32)p->count, .kind = kind, .index = index };
    p->count++;
    return true;
}

/* The sort's rule (as qsort's): negative if 'a' goes first. Far (large depth) first; then
 * the order of adding, so the sort gives the same picture every frame. The
 * void pointers are how qsort passes items of any type: we know they are
 * Painter3Items. */
static int farther_first(const void *a, const void *b)
{
    const Painter3Item *x = a, *y = b;
    if (x->depth > y->depth) return -1;
    if (x->depth < y->depth) return 1;
    return (x->order > y->order) - (x->order < y->order);
}

void painter3_sort(Painter3 *p)
{
    sort_array(p->items, (size_t)p->count, sizeof p->items[0], farther_first);   /* core/sort.h: SDL_qsort would allocate */
}
