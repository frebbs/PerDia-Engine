/* =============================================================================
 * physics/brushgrid3d.c: which brushes are where (see brushgrid3d.h)
 *
 * Building is two passes over the brushes: count how many each square
 * gets, turn the counts into where each square's list starts (a running
 * sum), then fill the lists.
 * ============================================================================= */
#include "physics/brushgrid3d.h"

#include <SDL3/SDL.h>

/* A listing holds a brush number in 16 bits; 'first' holds an offset into refs in 32. */
_Static_assert(BRUSHGRID3_MAX_BRUSHES <= 65536, "brush numbers must fit Uint16");

enum {
    WIDE_SQUARES = 48,     /* a brush over more squares than this is WIDE (in every set) */
    GATHER_SQUARES = 256,  /* a box over more squares than this: test every brush instead */
};
#define MIN_CELL 2.0f      /* metres: squares are never smaller (the method's, not a design number) */
#define MAX_SPAN 256.0f    /* metres: the grid covers at most this much round the middle of the brushes */

/* The squares a box covers seen from above, x r[0]..r[2] and z r[1]..r[3]
 * (clamped to the grid). */
static void square_range(const BrushGrid3 *g, float lo_x, float lo_z, float hi_x, float hi_z, int r[4])
{
    r[0] = SDL_clamp((int)SDL_floorf((lo_x - g->x0) / g->cell), 0, g->side_x - 1);
    r[1] = SDL_clamp((int)SDL_floorf((lo_z - g->z0) / g->cell), 0, g->side_z - 1);
    r[2] = SDL_clamp((int)SDL_floorf((hi_x - g->x0) / g->cell), 0, g->side_x - 1);
    r[3] = SDL_clamp((int)SDL_floorf((hi_z - g->z0) / g->cell), 0, g->side_z - 1);
}

/* qsort's comparison: two floats, smaller first. */
static int by_value(const void *a, const void *b)
{
    const float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

/* The median of the brushes' middles along x (axis 0) or z (axis 2): where
 * most of the level is. Scenery far off (mountains on a horizon) does not
 * move it, as it would move an average. */
static float median_middle(const Brush3 *brushes, int count, int axis)
{
    static float middles[BRUSHGRID3_MAX_BRUSHES];   /* static: 32 KB, off the stack */
    for (int i = 0; i < count; i++) {
        const Brush3 *b = &brushes[i];
        middles[i] = axis == 0 ? (b->mins.x + b->maxs.x) * 0.5f : (b->mins.z + b->maxs.z) * 0.5f;
    }
    SDL_qsort(middles, (size_t)count, sizeof middles[0], by_value);
    return middles[count / 2];
}

/* Sizes the grid to the brushes' boxes seen from above, at most MAX_SPAN
 * round where most brushes are. A brush beyond the grid falls in its edge
 * squares (square_range clamps), as does a trace out there: so it is still
 * found, only with the others at that edge. */
static void grid_setup(BrushGrid3 *g, const Brush3 *brushes, int count)
{
    const float mid_x = median_middle(brushes, count, 0), mid_z = median_middle(brushes, count, 2);
    float lo_x = brushes[0].mins.x, lo_z = brushes[0].mins.z;
    float hi_x = brushes[0].maxs.x, hi_z = brushes[0].maxs.z;
    for (int i = 1; i < count; i++) {
        lo_x = SDL_min(lo_x, brushes[i].mins.x);
        lo_z = SDL_min(lo_z, brushes[i].mins.z);
        hi_x = SDL_max(hi_x, brushes[i].maxs.x);
        hi_z = SDL_max(hi_z, brushes[i].maxs.z);
    }
    lo_x = SDL_max(lo_x, mid_x - MAX_SPAN * 0.5f);
    lo_z = SDL_max(lo_z, mid_z - MAX_SPAN * 0.5f);
    hi_x = SDL_min(hi_x, mid_x + MAX_SPAN * 0.5f);
    hi_z = SDL_min(hi_z, mid_z + MAX_SPAN * 0.5f);
    const float extent = SDL_max(hi_x - lo_x, hi_z - lo_z);
    g->cell = SDL_max(MIN_CELL, extent / (float)BRUSHGRID3_SIDE + 0.01f);
    g->x0 = lo_x;
    g->z0 = lo_z;
    g->side_x = SDL_clamp((int)SDL_ceilf((hi_x - lo_x) / g->cell), 1, BRUSHGRID3_SIDE);
    g->side_z = SDL_clamp((int)SDL_ceilf((hi_z - lo_z) / g->cell), 1, BRUSHGRID3_SIDE);
}

/* One pass over the brushes: 'fill' false counts each square's brushes into
 * counts[]; true writes them at cursor[] (where each square's list goes). */
static void grid_pass(BrushGrid3 *g, const Brush3 *brushes, int count, bool fill, int *counts, int *cursor)
{
    for (int i = 0; i < count; i++) {
        const Brush3 *b = &brushes[i];
        int r[4];
        square_range(g, b->mins.x, b->mins.z, b->maxs.x, b->maxs.z, r);
        if ((r[2] - r[0] + 1) * (r[3] - r[1] + 1) > WIDE_SQUARES) {
            if (fill) g->wide[i / 64] |= (Uint64)1 << (i % 64);
            continue;
        }
        for (int z = r[1]; z <= r[3]; z++) {
            for (int x = r[0]; x <= r[2]; x++) {
                /* unsigned: the square's number is never negative (square_range clamps). */
                const unsigned s = (unsigned)(z * g->side_x + x);
                if (s >= (unsigned)(BRUSHGRID3_SIDE * BRUSHGRID3_SIDE)) continue;   /* never: said for the analyser */
                if (fill) {
                    g->refs[cursor[s]++] = (Uint16)i;
                } else {
                    counts[s]++;
                }
            }
        }
    }
}

void brushgrid3_build(BrushGrid3 *g, const Brush3 *brushes, int count)
{
    SDL_memset(g, 0, sizeof *g);
    if (count <= 0 || count > BRUSHGRID3_MAX_BRUSHES) return;
    grid_setup(g, brushes, count);
    /* static: two arrays of 4096 ints are big for the stack; this is not
     * called from two threads at once (a level is one thread's). */
    static int counts[BRUSHGRID3_SIDE * BRUSHGRID3_SIDE], cursor[BRUSHGRID3_SIDE * BRUSHGRID3_SIDE];
    const int squares = g->side_x * g->side_z;
    if (squares < 1 || squares > BRUSHGRID3_SIDE * BRUSHGRID3_SIDE) {   /* never (grid_setup clamps): said for the analyser */
        SDL_memset(g, 0, sizeof *g);
        return;
    }
    SDL_memset(counts, 0, sizeof counts);
    grid_pass(g, brushes, count, false, counts, NULL);
    int total = 0;
    for (int s = 0; s < squares; s++) {
        g->first[s] = (Uint32)SDL_min(total, BRUSHGRID3_REFS);
        cursor[s] = total;
        total += counts[s];
    }
    if (total > BRUSHGRID3_REFS) {   /* too many to list: stay unbuilt (every brush tested) */
        SDL_memset(g, 0, sizeof *g);
        return;
    }
    g->first[squares] = (Uint32)total;
    grid_pass(g, brushes, count, true, counts, cursor);
    g->brush_count = count;
    g->built = true;
}

bool brushgrid3_gather(const BrushGrid3 *g, int count, Vec3 lo, Vec3 hi, Uint64 *set)
{
    if (!g->built) return false;
    int r[4];
    square_range(g, lo.x, lo.z, hi.x, hi.z, r);
    if ((r[2] - r[0] + 1) * (r[3] - r[1] + 1) > GATHER_SQUARES) return false;
    const int last = SDL_clamp(count, 0, BRUSHGRID3_MAX_BRUSHES);
    SDL_memcpy(set, g->wide, (size_t)((last + 63) / 64) * sizeof set[0]);   /* only the words 'count' brushes need */
    for (int z = r[1]; z <= r[3]; z++) {
        for (int x = r[0]; x <= r[2]; x++) {
            /* unsigned: the square's number is never negative (square_range clamps). */
            const unsigned s = (unsigned)(z * g->side_x + x);
            if (s >= (unsigned)(BRUSHGRID3_SIDE * BRUSHGRID3_SIDE)) continue;
            for (Uint32 k = g->first[s]; k < g->first[s + 1]; k++) set[g->refs[k] / 64] |= (Uint64)1 << (g->refs[k] % 64);
        }
    }
    /* Brushes added after the build: in no list, so every one of them. */
    for (int i = g->brush_count; i < last; i++) set[i / 64] |= (Uint64)1 << (i % 64);
    return true;
}

void brushset3_near(const BrushGrid3 *g, int count, Vec3 lo, Vec3 hi, BrushSet3 *s)
{
    const int last = SDL_clamp(count, 0, BRUSHGRID3_MAX_BRUSHES);
    s->words = (last + 63) / 64;
    if (brushgrid3_gather(g, count, lo, hi, s->bits)) return;
    SDL_memset(s->bits, 0, (size_t)s->words * sizeof s->bits[0]);
    for (int i = 0; i < last; i++) s->bits[i / 64] |= (Uint64)1 << (i % 64);
}

int brushset3_next(const BrushSet3 *s, int from)
{
    if (from < 0) from = 0;
    for (int w = from / 64; w < s->words; w++) {
        Uint64 bits = s->bits[w];
        if (w == from / 64) bits &= ~(Uint64)0 << (from % 64);   /* drop the ones before 'from' */
        /* __builtin_ctzll is not standard C: a built-in of GCC and Clang (the compilers this engine is built with). */
        if (bits != 0) return w * 64 + __builtin_ctzll(bits);   /* the lowest bit set: count its trailing zeros */
    }
    return -1;
}

int brushgrid3_floors(const BrushGrid3 *g, const Brush3 *brushes, int count, float x, float z, float min_normal_y, float *tops, int max)
{
    BrushSet3 s;
    brushset3_near(g, count, vec3(x, 0.0f, z), vec3(x, 0.0f, z), &s);   /* the column's square: heights do not matter */
    int n = 0;
    for (int i = brushset3_next(&s, 0); i >= 0 && n < max; i = brushset3_next(&s, i + 1)) {
        float top;   /* written by brush3_top_at only when it answers true */
        if (brush3_top_at(&brushes[i], x, z, min_normal_y, &top)) tops[n++] = top;
    }
    return n;
}

void brushgrid3_trace(const BrushGrid3 *g, const Brush3 *brushes, int count, Vec3 start, Vec3 end, Vec3 half, Trace3 *t)
{
    /* The squares under the move, grown by the box (heights do not matter to the grid). */
    const Vec3 lo = vec3(SDL_min(start.x, end.x) - half.x, 0.0f, SDL_min(start.z, end.z) - half.z);
    const Vec3 hi = vec3(SDL_max(start.x, end.x) + half.x, 0.0f, SDL_max(start.z, end.z) + half.z);
    BrushSet3 s;
    brushset3_near(g, count, lo, hi, &s);
    for (int i = brushset3_next(&s, 0); i >= 0 && !t->all_solid; i = brushset3_next(&s, i + 1)) {
        const Brush3 *b = &brushes[i];
        if (brush3_trace_may_touch(b, start, end, half)) brush3_trace_clip(t, b, i, start, end, half);
    }
}
