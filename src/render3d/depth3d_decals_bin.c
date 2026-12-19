/* =============================================================================
 * render3d/depth3d_decals_bin.c: each frame's decals in view, their rows and
 * their lists by box of the view (see depth3d_decals.h)
 *
 * Called by depth3_lights_prepare (depth3d_lights.c), which owns the lamps'
 * buffers the decals ride in, with the frame's boxes of the view (the
 * lamps' Depth3LightGrid: the very boxes engine_lit3d.glsl's cluster_box picks):
 *   1. depth3_decals_bin walks the pool from the YOUNGEST to the oldest. For
 *      each live decal: its life's fade and its growth now (the shaders'
 *      sums: dc3_life, dc3_grow), its box, the sphere round it, and the boxes
 *      of the view that sphere reaches (depth3_lamp_cells: the lamps' own
 *      test, conservative). None: out of view, skipped. Each seen one gets a
 *      RANK (0 the youngest) until DEPTH3_DECALS_SHOWN are seen (the older
 *      rest counted in 'unshown'), and its (box, rank) PAIRS are written,
 *      except where a box holds DEPTH3_DECALS_CELL_MAX already: walking from
 *      the youngest, each box keeps its youngest (the rest in 'cell_full').
 *   2. depth3_decals_write, into the mapped transfer buffer, writes each
 *      shown decal's seven rows, OLDEST FIRST (decal number j = shown - 1 -
 *      rank), then a table (for each box where its list starts and how long
 *      it is) and the lists, by a counting sort that fills each box's run
 *      from its end: the youngest last. So each list runs from the oldest to
 *      the youngest, and the shader lays the younger over the older.
 * Nothing is allocated: every array is the pass's (depth3d_decals_internal.h).
 * ============================================================================= */
#include "render3d/depth3d_decals_internal.h"

/* The boxes of the view decal 'box' can reach, into p->cells: their count (0: out of view). */
static int cells_of(struct Depth3DecalPass *p, const Depth3LightGrid *g, const Depth3DecalBox *box)
{
    /* The sphere round the box, as a point lamp of that reach: the lamps' test of the boxes. */
    const Depth3Lamp sphere = { .light = { .pos = box->at, .radius = depth3_decal_reach(box) } };
    const int n = depth3_lamp_cells(g, &sphere, p->cells, DEPTH3_CLUSTER_CELLS);
    return SDL_min(n, (int)DEPTH3_CLUSTER_CELLS);
}

/* The (box, rank) pairs of the decal of rank 'rank', its boxes in p->cells. */
static void add_pairs(struct Depth3DecalPass *p, int n, Uint32 rank)
{
    for (int k = 0; k < n; k++) {
        const Uint16 c = p->cells[k];
        if (p->refs >= DEPTH3_DECALS_MAX_REFS || p->cell_count[c] >= DEPTH3_DECALS_CELL_MAX) {
            p->stats.cell_full++;   /* a box full of younger ones, or the frame's pairs used up */
            continue;
        }
        p->pairs[p->refs++] = (Uint32)c << 16 | rank;
        p->cell_count[c]++;
    }
}

Uint32 depth3_decals_bin(Depth3 *d, const Depth3LightGrid *g)
{
    struct Depth3DecalPass *p = d->decals;
    if (p == NULL) return 0;
    p->shown = 0;
    p->refs = 0;
    p->written = false;
    p->stats.shown = p->stats.unshown = p->stats.cell_full = 0;
    if (!p->clocked || p->made == p->low) return 0;
    SDL_memset(p->cell_count, 0, sizeof p->cell_count);   /* sizeof an array member: all of it */
    for (Uint64 seq = p->made; seq-- > p->low;) {   /* the youngest first */
        const Uint32 slot = (Uint32)(seq % DEPTH3_DECALS_MAX);
        const Depth3DecalSlot *s = &p->ring[slot];
        const float age = depth3_decals_age(p, s->tick);
        const float strength = dc3_life(age, s->decal.life, s->decal.fade) * SDL_clamp(s->decal.color.a, 0.0f, 1.0f);
        if (strength <= 0.0f) continue;   /* its life is over */
        const float scale = dc3_grow(age, s->decal.grow);
        const Depth3DecalBox box = depth3_decal_box(&s->decal, scale);
        const int n = cells_of(p, g, &box);
        if (n == 0) continue;   /* out of view */
        if (p->shown >= DEPTH3_DECALS_SHOWN) {
            p->stats.unshown++;
            continue;
        }
        p->shown_slot[p->shown] = (Uint16)slot;
        p->shown_scale[p->shown] = scale;
        p->shown_strength[p->shown] = strength;
        add_pairs(p, n, p->shown);
        p->shown++;
    }
    p->stats.shown = p->shown;
    return p->shown;
}

Uint32 depth3_decals_write(Depth3 *d, float *rows, Uint32 first_row, Uint32 *words, Uint32 first_word)
{
    struct Depth3DecalPass *p = d->decals;
    if (p == NULL || p->shown == 0) return 0;
    const Uint32 shown = p->shown;
    for (Uint32 j = 0; j < shown; j++) {   /* oldest first: decal j is rank shown - 1 - j */
        const Uint32 rank = shown - 1u - j;
        depth3_decals_record(&p->ring[p->shown_slot[rank]].decal, p->shown_scale[rank], p->shown_strength[rank],
                             rows + (size_t)j * DEPTH3_DECAL_ROWS * 4u);
    }
    /* The table: each box's start (a word of 'cluster', counted from its
     * first) and count; its run filled from its end, so walking the pairs
     * from the youngest leaves each list oldest first. */
    Uint32 at = first_word + DEPTH3_CLUSTER_CELLS * 2u;
    for (int c = 0; c < DEPTH3_CLUSTER_CELLS; c++) {
        words[c * 2] = at;
        words[c * 2 + 1] = p->cell_count[c];
        at += p->cell_count[c];
        p->cell_next[c] = at - first_word;   /* one past its run's end, as an index into 'words' */
    }
    for (Uint32 i = 0; i < p->refs; i++) {
        const Uint32 c = p->pairs[i] >> 16, rank = p->pairs[i] & 0xffffu;
        words[--p->cell_next[c]] = shown - 1u - rank;
    }
    p->written = true;
    p->row_base = first_row;
    p->table_base = first_word;
    return at - first_word;
}
