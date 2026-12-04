/* =============================================================================
 * physics/blocks.c: solid boxes placed in the world (see blocks.h)
 * ============================================================================= */

#include "physics/blocks.h"

#include <SDL3/SDL.h>

void blocks_clear(Blocks *b)
{
    SDL_memset(b, 0, sizeof *b);   /* 'sizeof *b': the size of the Blocks it points at, not of the pointer */
}

int blocks_add(Blocks *b, Vec2 pos, Vec2 half, int kind, long tag)
{
    for (int i = 0; i < BLOCK_MAX; i++) {
        if (b->items[i].active) continue;
        /* A compound literal assigns the WHOLE struct: nothing of the block
         * that used this place before is left over. */
        b->items[i] = (Block){ .pos = pos, .half = half, .kind = kind, .tag = tag, .active = true };
        return i;
    }
    return -1;
}

void blocks_remove(Blocks *b, int index)
{
    if (index >= 0 && index < BLOCK_MAX) b->items[index].active = false;
}

int blocks_count(const Blocks *b)
{
    int n = 0;
    for (int i = 0; i < BLOCK_MAX; i++) n += b->items[i].active;   /* a bool counts as 0 or 1 */
    return n;
}

void blocks_collide(const Blocks *b, GroundBody *body, float half_width, float head, float feet)
{
    for (int i = 0; i < BLOCK_MAX; i++) {
        const Block *k = &b->items[i];
        if (!k->active) continue;
        const float left = k->pos.x - k->half.x, right = k->pos.x + k->half.x;
        const float top = k->pos.y - k->half.y, bottom = k->pos.y + k->half.y;
        /* Not touching: the body's box and the block's don't overlap. */
        if (body->pos.x + half_width <= left || body->pos.x - half_width >= right) continue;
        if (body->pos.y + feet <= top || body->pos.y - head >= bottom) continue;
        /* Which side did it come from? Where it was BEFORE the step says:
         * above the block (its feet were over the top), under it (its head
         * was below the bottom), or beside it. */
        if (body->prev_pos.y + feet <= top + 0.5f && body->vel.y >= 0.0f) {
            body->pos.y = top - feet;                 /* lands on it */
            body->vel.y = 0.0f;
            body->on_ground = true;
        } else if (body->prev_pos.y - head >= bottom - 0.5f && body->vel.y < 0.0f) {
            body->pos.y = bottom + head;              /* bumps its head */
            body->vel.y = 0.0f;
        } else if (body->prev_pos.x < k->pos.x) {
            body->pos.x = left - half_width;          /* stopped at its left side */
        } else {
            body->pos.x = right + half_width;         /* ...or its right */
        }
    }
}

/* Where along the path a-c (0 = at a, 1 = at c) it enters box 'k', or a
 * number above 1 if it never does. The "slab" method: a box is the overlap
 * of a vertical band and a horizontal band; the path is inside the box
 * while it is inside both, so it enters at the LATER of the two entries and
 * must not have left either band by then. */
static float path_entry(const Block *k, Vec2 a, Vec2 c)
{
    float enter = 0.0f, leave = 1.0f;
    const float from[2] = { a.x, a.y }, delta[2] = { c.x - a.x, c.y - a.y };
    const float lo[2] = { k->pos.x - k->half.x, k->pos.y - k->half.y }, hi[2] = { k->pos.x + k->half.x, k->pos.y + k->half.y };
    for (int axis = 0; axis < 2; axis++) {
        if (SDL_fabsf(delta[axis]) < 0.0001f) {       /* not moving along this axis: inside the band, or never */
            if (from[axis] < lo[axis] || from[axis] > hi[axis]) return 2.0f;
            continue;
        }
        float t0 = (lo[axis] - from[axis]) / delta[axis], t1 = (hi[axis] - from[axis]) / delta[axis];
        if (t0 > t1) { const float swap = t0; t0 = t1; t1 = swap; }
        enter = SDL_max(enter, t0);
        leave = SDL_min(leave, t1);
        if (enter > leave) return 2.0f;
    }
    return enter;
}

int blocks_on_path(const Blocks *b, Vec2 a, Vec2 c)
{
    int first = -1;
    float best = 2.0f;
    for (int i = 0; i < BLOCK_MAX; i++) {
        if (!b->items[i].active) continue;
        const float t = path_entry(&b->items[i], a, c);
        if (t <= 1.0f && t < best) {
            best = t;
            first = i;
        }
    }
    return first;
}

int blocks_at(const Blocks *b, Vec2 p)
{
    for (int i = 0; i < BLOCK_MAX; i++) {
        const Block *k = &b->items[i];
        if (k->active && SDL_fabsf(p.x - k->pos.x) <= k->half.x && SDL_fabsf(p.y - k->pos.y) <= k->half.y) return i;
    }
    return -1;
}
