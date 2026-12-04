/* =============================================================================
 * systems/worldchanges.c: what the player changed in a world made from a seed
 * (see worldchanges.h)
 *
 * The array is kept sorted by (chunk, index). Finding is a binary search;
 * adding moves the entries after the new one up a place (SDL_memmove: the
 * source and the destination overlap, which memcpy does not allow);
 * forgetting moves them down. A few thousand entries of 24 bytes is a few
 * tens of KB moved at worst, and a game changes its world a few times a
 * second at most.
 * ============================================================================= */

#include "systems/worldchanges.h"

#include <limits.h>   /* INT_MIN */
#include <SDL3/SDL.h>

/* Where (chunk, index) is, or would go: the first entry not before it.
 * 'lo' and 'hi' close in on that place; it is found when they meet. */
static int lower_bound(const WorldChanges *c, long chunk, int index)
{
    int lo = 0, hi = c->count;
    while (lo < hi) {
        const int mid = lo + (hi - lo) / 2;   /* (not (lo + hi) / 2: that can overflow for big numbers) */
        const WorldChange *e = &c->items[mid];
        if (e->chunk < chunk || (e->chunk == chunk && e->index < index)) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

static bool is_at(const WorldChanges *c, int at, long chunk, int index)
{
    return at < c->count && c->items[at].chunk == chunk && c->items[at].index == index;
}

/* Takes entry 'at' out, sliding the ones after it down a place. */
static void remove_at(WorldChanges *c, int at)
{
    SDL_memmove(&c->items[at], &c->items[at + 1], sizeof c->items[0] * (size_t)(c->count - at - 1));
    c->count--;
}

/* How long ago entry 'e' was written, in writes. Unsigned subtraction
 * wraps round, so this stays right even after next_stamp has gone past
 * the largest unsigned int and started again from 0. */
static unsigned int age(const WorldChanges *c, const WorldChange *e)
{
    return c->next_stamp - e->stamp;
}

/* Which entry the policy forgets to make room for a change in 'chunk'. */
static int victim(const WorldChanges *c, long chunk)
{
    int pick = 0;
    for (int i = 1; i < c->count; i++) {
        const WorldChange *e = &c->items[i], *p = &c->items[pick];
        if (c->policy == WORLDCHANGES_FORGET_FARTHEST) {
            /* The distance in chunks, as an unsigned long so that chunks
             * far apart (even LONG_MIN against LONG_MAX) cannot overflow. */
            const unsigned long de = e->chunk > chunk ? (unsigned long)e->chunk - (unsigned long)chunk : (unsigned long)chunk - (unsigned long)e->chunk;
            const unsigned long dp = p->chunk > chunk ? (unsigned long)p->chunk - (unsigned long)chunk : (unsigned long)chunk - (unsigned long)p->chunk;
            if (de > dp || (de == dp && age(c, e) > age(c, p))) pick = i;
        } else if (age(c, e) > age(c, p)) {
            pick = i;
        }
    }
    return pick;
}

void worldchanges_init(WorldChanges *c, WorldForget policy)
{
    SDL_memset(c, 0, sizeof *c);
    c->policy = policy;
}

void worldchanges_clear(WorldChanges *c)
{
    c->count = 0;
    c->next_stamp = 0;
    c->forgotten = 0;
}

bool worldchanges_set(WorldChanges *c, long chunk, int index, int state)
{
    int at = lower_bound(c, chunk, index);
    if (is_at(c, at, chunk, index)) {                 /* known already: a new state, no room needed */
        c->items[at].state = state;
        c->items[at].stamp = c->next_stamp++;
        return true;
    }
    if (c->count >= WORLDCHANGES_MAX) {
        c->forgotten++;
        if (c->policy == WORLDCHANGES_FORGET_NOTHING) return false;
        const int gone = victim(c, chunk);
        remove_at(c, gone);
        if (gone < at) at--;                          /* the new one's place slid down with the rest */
    }
    SDL_memmove(&c->items[at + 1], &c->items[at], sizeof c->items[0] * (size_t)(c->count - at));
    c->items[at] = (WorldChange){ .chunk = chunk, .index = index, .state = state, .stamp = c->next_stamp++ };
    c->count++;
    return true;
}

bool worldchanges_get(const WorldChanges *c, long chunk, int index, int *state)
{
    const int at = lower_bound(c, chunk, index);
    if (!is_at(c, at, chunk, index)) return false;
    if (state != NULL) *state = c->items[at].state;
    return true;
}

bool worldchanges_unset(WorldChanges *c, long chunk, int index)
{
    const int at = lower_bound(c, chunk, index);
    if (!is_at(c, at, chunk, index)) return false;
    remove_at(c, at);
    return true;
}

const WorldChange *worldchanges_of_chunk(const WorldChanges *c, long chunk, int *count)
{
    /* INT_MIN sorts before every index, so this is the chunk's first entry. */
    const int first = lower_bound(c, chunk, INT_MIN);
    int last = first;
    while (last < c->count && c->items[last].chunk == chunk) last++;
    *count = last - first;
    return *count > 0 ? &c->items[first] : NULL;
}
