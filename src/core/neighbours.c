/* =============================================================================
 * core/neighbours.c: the neighbour grid on the CPU (see neighbours.h)
 *
 * Every number here is a float or a Uint32 worked the way the GPU's shader
 * works it (assets/shaders/engine_neighbours.glsl), so the two agree bit for
 * bit: the cell of a point, the hash, the slot, the distance test.
 * ============================================================================= */

#include "core/neighbours.h"

#include <SDL3/SDL.h>
#include "core/prefix_sum.h"

/* True if x is a finite float (not infinite, not NaN). */
static bool is_finite(float x)
{
    return x == x && x - x == 0.0f;   /* NaN != NaN; inf - inf is NaN */
}

bool neighbour_grid_ok(const NeighbourGrid *g)
{
    if (g == NULL || !is_finite(g->cell) || !(g->cell > 0.0f)) return false;
    const float inverse = 1.0f / g->cell;
    if (!is_finite(inverse) || !(inverse > 0.0f)) return false;
    for (int a = 0; a < 3; a++) {
        if (!is_finite(g->origin[a])) return false;
    }
    if (g->hash_bits > 0) return g->hash_bits <= NEIGHBOUR_MAX_HASH_BITS;
    Uint64 cells = 1;
    for (int a = 0; a < 3; a++) {
        if (g->dims[a] < 1 || g->dims[a] > NEIGHBOUR_MAX_SIDE) return false;
        cells *= g->dims[a];   /* at most 2^48: no overflow in 64 bits */
    }
    return cells <= NEIGHBOUR_MAX_SLOTS;
}

Uint32 neighbour_grid_slots(const NeighbourGrid *g)
{
    if (!neighbour_grid_ok(g)) return 0;
    if (g->hash_bits > 0) return 1u << g->hash_bits;
    return g->dims[0] * g->dims[1] * g->dims[2];
}

float neighbour_grid_reach(const NeighbourGrid *g)
{
    if (!neighbour_grid_ok(g)) return 0.0f;
    double most = NEIGHBOUR_HASH_REACH;   /* U, the largest cell coordinate the guarantee covers */
    if (g->hash_bits == 0) most = (double)SDL_max(g->dims[0], SDL_max(g->dims[1], g->dims[2]));
    /* 8 * 2^-24 = 2^-21 a cell of U: twice the 3.01 * 2^-24 each coordinate
     * may be out (two points), and room for the distance test's own rounding. */
    const double keep = (most + 2.0) / 2097152.0;
    return (float)((double)g->cell * (1.0 - keep));
}

float neighbour_grid_inverse(const NeighbourGrid *g)
{
    return 1.0f / g->cell;
}

void neighbour_cell_of(const NeighbourGrid *g, const float *p, Sint32 out[3])
{
    const float inverse = neighbour_grid_inverse(g);
    for (int a = 0; a < 3; a++) {
        /* One rounding for the subtraction, one for the multiply: the GPU's
         * 'precise' expression is the same two. */
        const float diff = p[a] - g->origin[a];
        const float f = SDL_floorf(diff * inverse);
        const float lo = g->hash_bits > 0 ? -NEIGHBOUR_COORD_LIMIT : 0.0f;
        const float hi = g->hash_bits > 0 ? NEIGHBOUR_COORD_LIMIT : (float)(g->dims[a] - 1);
        out[a] = (Sint32)SDL_clamp(f, lo, hi);   /* clamped first: the conversion is always in range */
    }
}

/* The "lowbias32" mix (C. Wellons' hash prospector): a one-to-one map of
 * 32-bit numbers in which every input bit changes about half the output bits.
 * Unsigned arithmetic wraps: the same as GLSL's uint. */
static Uint32 mix32(Uint32 h)
{
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

Uint32 neighbour_hash(Sint32 x, Sint32 y, Sint32 z)
{
    /* Each coordinate's bits as unsigned (two's complement), mixed in one
     * after the other. (Multiplying each by a large odd number and joining
     * them with exclusive or, the usual quick hash, gives two blocks of
     * cells the same number too often: in a 32^3 block 7% more slots stayed
     * empty than by chance. This one is as even as chance:
     * tests/test_neighbours.c.) */
    return mix32((Uint32)x + mix32((Uint32)y + mix32((Uint32)z)));
}

bool neighbour_cell_inside(const NeighbourGrid *g, const Sint32 c[3])
{
    if (g->hash_bits > 0) return true;
    for (int a = 0; a < 3; a++) {
        if (c[a] < 0 || c[a] >= (Sint32)g->dims[a]) return false;
    }
    return true;
}

Uint32 neighbour_slot(const NeighbourGrid *g, const Sint32 c[3])
{
    if (g->hash_bits > 0) return neighbour_hash(c[0], c[1], c[2]) & ((1u << g->hash_bits) - 1u);
    return (Uint32)c[0] + g->dims[0] * ((Uint32)c[1] + g->dims[1] * (Uint32)c[2]);
}

bool neighbour_sort_cpu(const NeighbourGrid *g, const float *positions, Uint32 stride, Uint32 n, const NeighbourSort *out)
{
    if (!neighbour_grid_ok(g) || positions == NULL || out == NULL || out->count == NULL || out->start == NULL ||
        out->order == NULL || out->slot == NULL || stride < 3 || n > NEIGHBOUR_MAX_PARTICLES) {
        return false;
    }
    const Uint32 slots = neighbour_grid_slots(g);
    SDL_memset(out->count, 0, sizeof(Uint32) * slots);
    for (Uint32 i = 0; i < n; i++) {   /* 1. each particle's slot, and the counts */
        Sint32 c[3];
        neighbour_cell_of(g, &positions[(size_t)i * stride], c);
        out->slot[i] = neighbour_slot(g, c);
        out->count[out->slot[i]]++;
    }
    (void)prefix_sum_exclusive(out->count, out->start, slots);   /* 2. where each slot starts */
    /* 3. into place: 'start' is borrowed as each slot's next free place
     * while filling, then moved back by the counts (the stable way, with no
     * second array). */
    for (Uint32 i = 0; i < n; i++) out->order[out->start[out->slot[i]]++] = i;
    for (Uint32 s = 0; s < slots; s++) out->start[s] -= out->count[s];
    return true;
}

Uint32 neighbour_find_cpu(const NeighbourGrid *g, const NeighbourSort *s, const float *positions, Uint32 stride,
                          const float *p, float radius, Uint32 *out, Uint32 max)
{
    if (!(radius > 0.0f) || radius > neighbour_grid_reach(g)) return 0;
    const float r2 = radius * radius;
    Sint32 home[3];
    neighbour_cell_of(g, p, home);
    Uint32 found = 0;
    for (int i = 0; i < 27; i++) {   /* the 27 cells round home, as the GLSL's loop: x fastest */
        const Sint32 c[3] = { home[0] + i % 3 - 1, home[1] + (i / 3) % 3 - 1, home[2] + i / 9 - 1 };
        if (!neighbour_cell_inside(g, c)) continue;
        const Uint32 slot = neighbour_slot(g, c);
        for (Uint32 k = s->start[slot]; k < s->start[slot + 1]; k++) {
            const float *q = &positions[(size_t)s->order[k] * stride];
            if (g->hash_bits > 0) {   /* a collision's particle belongs to another cell */
                Sint32 own[3];
                neighbour_cell_of(g, q, own);
                if (own[0] != c[0] || own[1] != c[1] || own[2] != c[2]) continue;
            }
            const float dx = q[0] - p[0], dy = q[1] - p[1], dz = q[2] - p[2];
            const float d2 = (dx * dx + dy * dy) + dz * dz;
            if (d2 < r2) {
                if (found < max) out[found] = s->order[k];
                found++;
            }
        }
    }
    return found;
}
